#include "TippyOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <set>
#include <utility>

#include <boost/log/trivial.hpp>
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <wx/translation.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/AskTippyDialog.hpp"
#include "slic3r/GUI/FleetPanel.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GLTexture.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIANoticesGUI.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/NIAMotionGUI.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

namespace Slic3r { namespace GUI {

namespace {
constexpr int kReadEveryMs = 15000;
constexpr int kFrameMs     = 80; // Tippy alive: about 12 frames a second
constexpr int kMomentMs    = 8000; // a milestone's line beside Tippy

// Never freed: the pictures live as long as the process. At exit there is no current GL context to free them in.
TippyOverlay *s_tippy = nullptr;
bool          s_thinking = false; // Ask Tippy is waiting for an answer (main thread)

int64_t now_ms() { return GLCanvas3D::timestamp_now(); }

std::string why_it_needs_you(const Tippy::Cause &cause)
{
    switch (cause.reason) {
    case Fleet::Reason::FirmwareNotReady:
        return cause.detail.empty() ? _u8L("its firmware is not ready") : cause.detail;
    case Fleet::Reason::PrintError: return _u8L("its last print ended in an error");
    case Fleet::Reason::Paused: return _u8L("its print is paused");
    case Fleet::Reason::StartOpen: return _u8L("a Start sent from this app is not settled");
    default: break;
    }
    return _u8L("it is waiting for a person");
}

// One line of the "what Tippy sees" box.
std::string line(const Tippy::Cause &cause)
{
    using K = Tippy::Cause::Kind;
    switch (cause.kind) {
    case K::SliceError: return _u8L("The last slice failed; its notification says why.");
    // TRN %1% is a printer's name, %2% why it needs a person.
    case K::NeedsYou: return format(_u8L("%1% needs you: %2%."), cause.printer, why_it_needs_you(cause));
    case K::Slicing: return _u8L("The plate is being sliced.");
    case K::Printing: {
        const int percent = int(std::lround(cause.progress * 100.));
        if (cause.detail.empty())
            // TRN %1% is a printer's name, %2% a percentage (a number).
            // xgettext:no-c-format, no-boost-format
            return format(_u8L("%1% is printing: %2%%%."), cause.printer, percent);
        // TRN %1% is a printer's name, %2% a file name, %3% a percentage (a number).
        // xgettext:no-c-format, no-boost-format
        return format(_u8L("%1% is printing %2%: %3%%%."), cause.printer, cause.detail, percent);
    }
    // TRN %1% is a printer's name.
    case K::Heating: return format(_u8L("%1% is heating up."), cause.printer);
    case K::Done:
        if (cause.detail.empty())
            // TRN %1% is a printer's name.
            return format(_u8L("%1% finished its print."), cause.printer);
        // TRN %1% is a printer's name, %2% a file name.
        return format(_u8L("%1% finished %2%."), cause.printer, cause.detail);
    case K::Away: return _u8L("Nothing is busy and you have been away for a while, so Tippy is resting.");
    case K::Quiet: break;
    }
    if (cause.count == 0)
        return _u8L("Nothing is going on.");
    // TRN %1% is a number of printers.
    return format(into_u8(_L_PLURAL("Nothing is going on; %1% printer is idle or away.", "Nothing is going on; %1% printers are idle or away.",
                                    cause.count)),
                  cause.count);
}
} // namespace

TippyOverlay &TippyOverlay::get()
{
    if (s_tippy == nullptr)
        s_tippy = new TippyOverlay();
    return *s_tippy;
}

void TippyOverlay::shutdown()
{
    if (s_tippy == nullptr)
        return;
    s_tippy->m_timer.Stop();
    s_tippy->m_anim.Stop();
    s_tippy->m_alive->store(false);
    s_tippy->m_stop->store(true);
    if (s_tippy->m_reader.joinable())
        s_tippy->m_reader.join();
}

void TippyOverlay::set_thinking(bool thinking)
{
    if (s_thinking == thinking)
        return;
    s_thinking = thinking;
    if (Plater *plater = wxGetApp().plater())
        if (GLCanvas3D *canvas = plater->get_current_canvas3D())
            canvas->set_as_dirty();
}

bool TippyOverlay::enabled()
{
    const AppConfig *config = wxGetApp().app_config;
    if (config == nullptr)
        return true;
    const std::string value = config->get("nia_tippy");
    return value != "false" && value != "0";
}

TippyOverlay::TippyOverlay()
{
    m_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent &) { tick(); });
    m_anim.Bind(wxEVT_TIMER, [this](wxTimerEvent &) { anim_tick(); });
}

TippyOverlay::~TippyOverlay()
{
    m_timer.Stop();
    m_anim.Stop();
    m_stop->store(true);
    if (m_reader.joinable())
        m_reader.join();
}

void TippyOverlay::touch()
{
    // Back from away: draw again now, so Tippy wakes with the first touch instead of at the next tick.
    if (m_mood == Tippy::Mood::Asleep)
        if (Plater *plater = wxGetApp().plater())
            if (GLCanvas3D *canvas = plater->get_current_canvas3D())
                canvas->set_as_dirty();
}

void TippyOverlay::start()
{
    if (m_started || !m_alive->load())
        return;
    m_started = true;
    read_printers();
    m_timer.Start(kReadEveryMs);
}

void TippyOverlay::tick()
{
    if (!m_alive->load() || wxGetApp().is_closing() || !enabled())
        return;
    // Printers are read only while Tippy is drawn: on another page (or hidden) nothing is read.
    if (now_ms() - m_last_drawn > 2 * kReadEveryMs)
        return;
    read_printers();
    check_milestones();
    // Time passes for "away" too: the shown canvas draws again, which decides the mood afresh.
    if (Plater *plater = wxGetApp().plater())
        if (GLCanvas3D *canvas = plater->get_current_canvas3D())
            canvas->set_as_dirty();
}

void TippyOverlay::read_printers()
{
    std::vector<FleetPanel::Printer> printers;
    for (const FleetPanel::Printer &p : FleetPanel::printers())
        if (!p.host.empty())
            printers.push_back(p);
    // A pass started for another list is dropped when its result arrives (see m_generation).
    std::string key;
    for (const FleetPanel::Printer &p : printers)
        key += p.name + '\n' + p.host + '\n';
    if (key != m_list_key) {
        m_list_key = key;
        ++m_generation;
    }
    if (printers.empty()) {
        m_printers.clear();
        m_heaters.clear();
        return;
    }
    if (m_reading->exchange(true))
        return; // the last pass is still reading
    if (m_reader.joinable())
        m_reader.join(); // it has finished: its flag was clear
    m_reader = std::thread([printers, heaters = m_heaters, alive = m_alive, stop = m_stop, reading = m_reading, generation = m_generation] {
        std::vector<Tippy::Printer>                    read;
        std::map<std::string, std::vector<std::string>> lists;
        // Whatever happens below, the flag is cleared, so a failed pass never stops the next one.
        struct Clear
        {
            std::shared_ptr<std::atomic<bool>> flag;
            ~Clear() { flag->store(false); }
        } clear{reading};
        try {
            for (const FleetPanel::Printer &p : printers) {
                if (stop->load())
                    break;
                Fleet::Reading reading_one;
                try {
                    const auto listed = heaters.find(p.host);
                    reading_one = FleetPanel::read_status(p.host, stop, listed == heaters.end() ? std::vector<std::string>() : listed->second);
                    // From this app's own record, not from the printer (as on the Printers side).
                    reading_one.start_open = U1Jobs::unresolved(p.host).has_value();
                } catch (const std::exception &e) {
                    BOOST_LOG_TRIVIAL(warning) << "Tippy: reading " << p.host << " failed: " << e.what();
                    reading_one             = Fleet::Reading{};
                    reading_one.has_address = true;
                }
                const Fleet::Verdict verdict = Fleet::classify(reading_one);
                Tippy::Printer       t;
                t.name             = p.name;
                t.look             = Fleet::look(reading_one, verdict);
                t.reason           = verdict.reason;
                t.progress         = reading_one.progress;
                t.filename         = reading_one.filename;
                t.firmware_message = reading_one.firmware_message;
                read.push_back(std::move(t));
                if (!reading_one.available_heaters.empty())
                    lists[p.host] = reading_one.available_heaters;
            }
        } catch (const std::exception &e) {
            BOOST_LOG_TRIVIAL(error) << "Tippy: a printer pass failed: " << e.what();
            return;
        }
        if (stop->load() || !alive->load())
            return;
        wxGetApp().CallAfter([alive, generation, read = std::move(read), lists = std::move(lists)]() mutable {
            if (!alive->load() || wxGetApp().is_closing() || s_tippy == nullptr || s_tippy->m_generation != generation)
                return;
            s_tippy->m_printers = std::move(read);
            s_tippy->m_heaters  = std::move(lists);
            if (Plater *plater = wxGetApp().plater())
                if (GLCanvas3D *canvas = plater->get_current_canvas3D())
                    canvas->set_as_dirty();
        });
    });
}

GLTexture *TippyOverlay::texture(Tippy::Mood mood)
{
    const size_t i = size_t(mood);
    if (m_textures[i] == nullptr && !m_texture_failed[i]) {
        auto tex = std::make_unique<GLTexture>();
        const std::string path = resources_dir() + "/images/tippy/tippy_" + Tippy::mood_name(mood) + ".png";
        if (tex->load_from_file(path, true, GLTexture::None, false))
            m_textures[i] = std::move(tex);
        else {
            m_texture_failed[i] = true;
            BOOST_LOG_TRIVIAL(error) << "Tippy: cannot load " << path;
        }
    }
    return m_textures[i].get();
}

GLTexture *TippyOverlay::layer(const std::string &name)
{
    if (const auto it = m_layers.find(name); it != m_layers.end())
        return it->second.get();
    if (m_layer_failed.count(name) != 0)
        return nullptr;
    auto              tex  = std::make_unique<GLTexture>();
    const std::string path = resources_dir() + "/images/tippy/" + name;
    if (!tex->load_from_file(path, true, GLTexture::None, false)) {
        m_layer_failed[name] = true;
        BOOST_LOG_TRIVIAL(error) << "Tippy: cannot load " << path;
        return nullptr;
    }
    return (m_layers[name] = std::move(tex)).get();
}

Tippy::Travel TippyOverlay::travel(Tippy::Mood mood)
{
    if (!m_travel_read) {
        m_travel_read = true;
        // How far each pupil may move inside its eyeball, measured from the pictures; both eyes move together, so
        // each way the lesser of the two, and never more than 10 pixels of the picture (a glance, not a roll).
        const std::string path = resources_dir() + "/images/tippy/tippy_alive.json";
        try {
            std::ifstream        in(path);
            const nlohmann::json doc = nlohmann::json::parse(in);
            for (int m = 0; m < 6; ++m) {
                const char *name = Tippy::mood_name(Tippy::Mood(m));
                if (!doc["moods"].contains(name))
                    continue;
                Tippy::Travel t{10.f, 10.f, 10.f, 10.f};
                for (const auto &eye : doc["moods"][name]["eyes"]) {
                    const auto &w = eye["travel"];
                    t.left        = std::min(t.left, w[0].get<float>());
                    t.right       = std::min(t.right, w[1].get<float>());
                    t.up          = std::min(t.up, w[2].get<float>());
                    t.down        = std::min(t.down, w[3].get<float>());
                }
                m_travel[m] = t;
            }
        } catch (const std::exception &e) {
            BOOST_LOG_TRIVIAL(error) << "Tippy: cannot read " << path << ": " << e.what();
        }
    }
    const auto it = m_travel.find(int(mood));
    return it == m_travel.end() ? Tippy::Travel{} : it->second;
}

bool TippyOverlay::moves_now()
{
    // A3's rules (the setting and the system's reduced motion), and only while the app's window is in front.
    return NIAMotion::allowed() && wxGetApp().mainframe != nullptr && wxGetApp().mainframe->IsActive();
}

void TippyOverlay::anim_tick()
{
    if (!m_alive->load() || wxGetApp().is_closing() || !enabled() || !moves_now() || now_ms() - m_last_drawn > 1000) {
        m_anim.Stop();
        return;
    }
    if (Plater *plater = wxGetApp().plater())
        if (GLCanvas3D *canvas = plater->get_current_canvas3D())
            canvas->set_as_dirty();
}

void TippyOverlay::check_milestones()
{
    AppConfig *config = wxGetApp().app_config;
    if (config == nullptr)
        return;
    // The records are read again only when the journal changed (this app's count, or the folder's time).
    const unsigned long long generation = U1Jobs::journal_generation();
    const long long          changed    = U1Jobs::journal_changed_ms();
    if (generation == m_milestone_generation && changed == m_milestone_changed)
        return;
    m_milestone_generation = generation;
    m_milestone_changed    = changed;
    // What has been celebrated: "-" and then each milestone's id, "|" between. The first time, every milestone the
    // records already reached is taken as celebrated, so an existing history brings no burst of moments.
    const std::string     seen_text = config->get("nia_tippy_milestones");
    const bool            first     = seen_text.empty();
    std::set<std::string> seen;
    for (size_t at = 0; at <= seen_text.size();) {
        const size_t bar = seen_text.find('|', at);
        const std::string id = seen_text.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
        if (!id.empty() && id != "-")
            seen.insert(id);
        if (bar == std::string::npos)
            break;
        at = bar + 1;
    }
    std::vector<Tippy::Milestone> fresh;
    for (const Tippy::Milestone &m : Tippy::milestones(U1Jobs::load_all()))
        if (seen.insert(m.id).second)
            fresh.push_back(m);
    if (!first && fresh.empty())
        return;
    std::string text = "-";
    for (const std::string &id : seen)
        text += "|" + id;
    config->set("nia_tippy_milestones", text);
    config->save();
    if (first || fresh.empty())
        return;
    // One moment for the newest.
    const Tippy::Milestone &m = fresh.back();
    if (m.printer.empty())
        m_moment = m.count == 1 ? _u8L("The first print sent from NIA has finished.") :
                                  // TRN %1% is a number of prints, 10 or more.
                                  format(_u8L("%1% prints sent from NIA have finished."), m.count);
    else
        m_moment = m.count == 1 ? format(_u8L("%1% has finished its first print from NIA."), nia_printer_name(m.printer)) :
                                  // TRN %1% is a printer's name, %2% a number of prints, 10 or more.
                                  format(_u8L("%1% has finished %2% prints from NIA."), nia_printer_name(m.printer), m.count);
    m_moment_until = now_ms() + kMomentMs;
    m_motion.react(Tippy::Reaction::Hop, now_ms());
    BOOST_LOG_TRIVIAL(info) << "Tippy: milestone " << m.id << ": " << m_moment;
    if (Plater *plater = wxGetApp().plater())
        if (GLCanvas3D *canvas = plater->get_current_canvas3D())
            canvas->set_as_dirty();
}

void TippyOverlay::render(GLCanvas3D &canvas, float bottom_px)
{
    if (!enabled() || !m_alive->load())
        return;
    m_last_drawn = now_ms();
    start();

    Tippy::Inputs in;
    if (Plater *plater = wxGetApp().plater()) {
        in.slicing = plater->is_background_process_slicing();
        if (NotificationManager *notices = plater->get_notification_manager())
            in.slice_error = notices->has_slicing_error();
    }
    in.printers = m_printers;
    const int64_t now = now_ms();
    // Away: no mouse or key event anywhere in the app (GUI_App::FilterEvent keeps the time).
    in.away_ms = std::max(wxGetApp().input_idle_ms(), 0);
    Tippy::Verdict verdict = Tippy::decide(in);
    // Ask Tippy is waiting for an answer: the busy face, unless something is wrong.
    if (s_thinking && verdict.mood != Tippy::Mood::Error)
        verdict.mood = Tippy::Mood::Slicing;

    // A new mood fades in over the previous one (NIA small motion); at once when motion is off.
    if (verdict.mood != m_mood) {
        m_previous = m_mood;
        m_mood     = verdict.mood;
        m_fade.jump(false, now);
        // Tippy alive: a short reaction to what just happened (a finished print, something wrong, waking).
        if (const Tippy::Reaction r = Tippy::reaction_to(m_previous, m_mood); r != Tippy::Reaction::None)
            m_motion.react(r, now);
    }
    // Tippy alive moves only under A3's rules and while the app's window is in front; it draws again about 12 times
    // a second while it does (m_anim), and not at all otherwise.
    const bool moving = moves_now();
    if (moving != m_moving) {
        m_moving = moving;
        BOOST_LOG_TRIVIAL(info) << "Tippy: alive " << (moving ? "on" : "off") << " (small motion allowed: " << NIAMotion::allowed()
                                << ", window in front: " << (wxGetApp().mainframe != nullptr && wxGetApp().mainframe->IsActive()) << ")";
    }
    if (moving && !m_anim.IsRunning())
        m_anim.Start(kFrameMs);
    if (NIAMotion::allowed())
        m_fade.update(true, now);
    else
        m_fade.jump(true, now);
    if (m_fade.moving())
        canvas.request_extra_frame();

    GLTexture *current  = texture(m_mood);
    GLTexture *previous = m_fade.amount() < 1. ? texture(m_previous) : nullptr;
    if (current == nullptr)
        return;

    ImGuiWrapper &imgui = *wxGetApp().imgui();
    const float   scale = imgui.get_font_size() / 15.f;
    const float   pad   = 6.f * scale;
    const float   img_h = 84.f * scale;
    const float   img_w = img_h * float(current->get_width()) / float(std::max(1, int(current->get_height())));
    const float   bar_h = verdict.progress >= 0. ? 6.f * scale : 0.f;
    const ImVec2  tile(img_w + 2.f * pad, img_h + 2.f * pad + (bar_h > 0.f ? bar_h + pad : 0.f));
    const ImVec2  display = ImGui::GetIO().DisplaySize;
    const ImVec2  pos(8.f * scale, display.y - bottom_px - 8.f * scale - tile.y);

    // The eyes follow the cursor while it moves over the view, measured from Tippy across half the view.
    const ImGuiIO &io = ImGui::GetIO();
    if (moving && io.MousePos.x >= 0.f && io.MousePos.y >= 0.f && (io.MouseDelta.x != 0.f || io.MouseDelta.y != 0.f)) {
        const ImVec2 centre(pos.x + tile.x * 0.5f, pos.y + tile.y * 0.4f);
        m_motion.look_at((io.MousePos.x - centre.x) / std::max(1.f, display.x * 0.5f), (io.MousePos.y - centre.y) / std::max(1.f, display.y * 0.5f), now);
    }
    const Tippy::Pose pose = moving ? m_motion.pose(m_mood, now) : Tippy::Pose{};

    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(tile, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##nia_tippy", nullptr, flags)) {
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImVec2 a   = ImGui::GetWindowPos();
        const ImVec2 b(a.x + tile.x, a.y + tile.y);
        // The soft violet tile of Tippy's logo (#C4B5FD): the picture reads on dark and light themes alike.
        draw->AddRectFilled(a, b, IM_COL32(196, 181, 253, 235), 10.f * scale);
        const ImVec2 ia(a.x + pad, a.y + pad), ib(a.x + pad + img_w, a.y + pad + img_h);
        const float  f = float(m_fade.amount());
        if (previous != nullptr && f < 1.f)
            draw->AddImage((ImTextureID)(intptr_t) previous->get_id(), ia, ib, ImVec2(0, 0), ImVec2(1, 1),
                           IM_COL32(255, 255, 255, int(255.f * (1.f - f))));
        // Tippy alive: the picture posed (scaled about its bottom middle, moved), over the whole view so a hop may
        // leave the tile; eyes, pupils and blinks as their own pictures for the moods with open eyes.
        const float  w = img_w * pose.sx, h = img_h * pose.sy;
        const ImVec2 bottom((ia.x + ib.x) * 0.5f + pose.dx * img_h, ib.y + pose.dy * img_h);
        const ImVec2 pa(bottom.x - w * 0.5f, bottom.y - h), pb(bottom.x + w * 0.5f, bottom.y);
        const ImU32  tint = IM_COL32(255, 255, 255, int(255.f * f));
        draw->PushClipRectFullScreen();
        const std::string name  = Tippy::mood_name(m_mood);
        GLTexture        *eyes  = moving && Tippy::has_open_eyes(m_mood) ? layer("tippy_" + name + (pose.blink ? "_blink.png" : "_eyes.png")) : nullptr;
        GLTexture        *left  = eyes != nullptr && !pose.blink ? layer("tippy_" + name + "_pupil0.png") : nullptr;
        GLTexture        *right = eyes != nullptr && !pose.blink ? layer("tippy_" + name + "_pupil1.png") : nullptr;
        if (eyes != nullptr && (pose.blink || (left != nullptr && right != nullptr))) {
            draw->AddImage((ImTextureID)(intptr_t) eyes->get_id(), pa, pb, ImVec2(0, 0), ImVec2(1, 1), tint);
            if (!pose.blink) {
                // The pupils' offset, in pixels of the 256-high picture, as drawn.
                const auto   off = Tippy::pupil_offset(pose.look_x, pose.look_y, travel(m_mood));
                const ImVec2 d(off.first * h / 256.f, off.second * h / 256.f);
                for (GLTexture *pupil : {left, right})
                    draw->AddImage((ImTextureID)(intptr_t) pupil->get_id(), ImVec2(pa.x + d.x, pa.y + d.y), ImVec2(pb.x + d.x, pb.y + d.y),
                                   ImVec2(0, 0), ImVec2(1, 1), tint);
            }
        } else
            draw->AddImage((ImTextureID)(intptr_t) current->get_id(), pa, pb, ImVec2(0, 0), ImVec2(1, 1), tint);
        if (pose.zs >= 0.f) {
            // Asleep: three z's drifting up from the top right, each fading in and out.
            for (int i = 0; i < 3; ++i) {
                const float t = std::fmod(pose.zs + float(i) / 3.f, 1.f);
                const float size = ImGui::GetFontSize() * (0.8f + 0.6f * t);
                draw->AddText(ImGui::GetFont(), size, ImVec2(pb.x - w * 0.22f + t * w * 0.12f, pa.y + h * 0.18f - t * h * 0.38f),
                              IM_COL32(91, 33, 182, int(230.f * std::sin(3.14159265f * t))), "z");
            }
        }
        draw->PopClipRect();
        if (bar_h > 0.f) {
            // Following the furthest print.
            const ImVec2 ba(a.x + pad, ib.y + pad), bb(a.x + tile.x - pad, ib.y + pad + bar_h);
            draw->AddRectFilled(ba, bb, IM_COL32(255, 255, 255, 200), bar_h * 0.5f);
            const float x = ba.x + (bb.x - ba.x) * float(std::clamp(verdict.progress, 0., 1.));
            if (x > ba.x)
                draw->AddRectFilled(ba, ImVec2(x, bb.y), IM_COL32(124, 58, 237, 255), bar_h * 0.5f);
        }
        ImGui::SetCursorPos(ImVec2(0.f, 0.f));
        if (ImGui::InvisibleButton("##nia_tippy_button", tile)) {
            m_open = !m_open;
            m_motion.react(Tippy::Reaction::Nod, now); // a nod when clicked
        }
        if (ImGui::IsItemHovered() && !m_open)
            ImGui::SetTooltip("%s", _u8L("Tippy: click to see what it is reacting to").c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);

    if (now < m_moment_until && !m_moment.empty() && !m_open) {
        // A milestone from the job records, beside Tippy for a few seconds.
        ImGui::SetNextWindowPos(ImVec2(pos.x + tile.x + 8.f * scale, pos.y + tile.y), ImGuiCond_Always, ImVec2(0.f, 1.f));
        imgui.push_common_window_style(scale);
        if (ImGui::Begin("##nia_tippy_moment", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs)) {
            ImGui::PushTextWrapPos(360.f * scale);
            ImGui::TextUnformatted(m_moment.c_str());
            ImGui::TextUnformatted(_u8L("From Print history.").c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::End();
        imgui.pop_common_window_style();
    }

    if (!m_open)
        return;
    // What Tippy is reacting to, beside it.
    ImGui::SetNextWindowPos(ImVec2(pos.x + tile.x + 8.f * scale, pos.y + tile.y), ImGuiCond_Always, ImVec2(0.f, 1.f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.f, 0.f), ImVec2(420.f * scale, display.y));
    const ImGuiWindowFlags box_flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNav |
                                       ImGuiWindowFlags_NoFocusOnAppearing;
    // Orca's own window look, light or dark with the app.
    imgui.push_common_window_style(scale);
    if (ImGui::Begin("##nia_tippy_box", nullptr, box_flags)) {
        ImGui::PushTextWrapPos(400.f * scale);
        ImGui::TextUnformatted(_u8L("What Tippy is reacting to").c_str());
        ImGui::Separator();
        for (const Tippy::Cause &cause : verdict.causes)
            ImGui::BulletText("%s", line(cause).c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        imgui.push_cancel_button_style();
        if (ImGui::Button(_u8L("Ask Tippy...").c_str())) {
            m_open = false;
            // Not on the stack of the overlay's drawing: the window is made and shown afterwards.
            wxGetApp().CallAfter([] {
                if (!wxGetApp().is_closing())
                    AskTippyDialog::open(wxGetApp().mainframe);
            });
        }
        ImGui::SameLine();
        if (ImGui::Button(_u8L("Close").c_str()))
            m_open = false;
        ImGui::SameLine();
        if (ImGui::Button(_u8L("Hide Tippy").c_str())) {
            m_open = false;
            if (AppConfig *config = wxGetApp().app_config)
                config->set_bool("nia_tippy", false);
        }
        const bool hide_hovered = ImGui::IsItemHovered();
        imgui.pop_cancel_button_style();
        if (hide_hovered)
            ImGui::SetTooltip("%s", _u8L("Preferences > General > Show Tippy brings it back.").c_str());
    }
    ImGui::End();
    imgui.pop_common_window_style();
}

}} // namespace Slic3r::GUI
